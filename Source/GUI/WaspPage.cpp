#include "Pages.h"
#include "PageHelpers.h"

using namespace Theme;
using namespace PageHelpers;

//==============================================================================
WaspSection::WaspSection (SwarmnessAudioProcessor& p)
    : EffectPage (p, Chain::drive, ParamIDs::drvOn, "WASP", "overdrive",
                  "WASP - an overdrive in front of the AMP: TIGHT (the precision metal drive), BOOST (clean), SMOOTH (the classic mid hump) "
                  "or RASP (a distortion). Or NAM: any pedal as a capture. The pictures: its response and how it clips",
                  "WASP on / off"),
      modeSelector (*p.getAPVTS().getParameter (ParamIDs::drvNam), { "WASP", "NAM" }),
      characterSelector (*p.getAPVTS().getParameter (ParamIDs::drvCharacter), { "TIGHT", "BOOST", "SMOOTH", "RASP" })
{
    using namespace ParamIDs;
    setBufferedToImage (true);
    modeSelector.setTooltip ("WASP: the built-in tight overdrive.  NAM: a pedal capture (.nam) - any overdrive, boost or fuzz from TONE3000");
    addAndMakeVisible (modeSelector);
    characterSelector.setTooltip ("Character - the same circuit, four sets of parts.  TIGHT: the modern precision metal drive, asymmetric hard clipping.  "
                                  "BOOST: a transparent clean boost, flat to the lows, no clipper.  SMOOTH: the classic mid-focused overdrive, soft symmetric clipping.  "
                                  "RASP: a hard-clipping distortion - grainy, saturated, fuzz-like at the top of DRIVE");
    addAndMakeVisible (characterSelector);

    volumeKnob.attach (state, drvVolume, "VOLUME: output level - 5 is about unity at a medium DRIVE; crank it to slam the amp's input");
    driveKnob .attach (state, drvDrive,  "DRIVE: from a tight boost to a hard, square overdrive - the op-amp's gain into diodes to ground that clip one side first (asymmetric hard clipping)");
    brightKnob.attach (state, drvBright, "BRIGHT: output voicing - darker and smoother down, more bite and pick attack up");
    attackKnob.attach (state, drvAttack, "ATTACK: tightens the low end in front of the clipping - up for chugs that stay tight on a high-gain amp, down for a full-range boost");
    gateKnob  .attach (state, drvGate,   "GATE: noise gate keyed from your guitar (0 = off, then -75 .. -20 dBFS): opens on the pick a moment early, shuts fast after a mute and gently on a decay - silences the hiss of the drive and the amp behind it");
    namInputKnob .attach (state, drvNamInput,  "INPUT: level into the pedal capture, 5 = as captured (+/-18 dB) - more = the pedal's DRIVE");
    namOutputKnob.attach (state, drvNamOutput, "OUTPUT: level after the capture, 5 = as captured (+/-18 dB) - the pedal's LEVEL");
    for (auto* k : { &volumeKnob, &driveKnob, &brightKnob, &attackKnob, &gateKnob })
        addAndMakeVisible (k);
    for (auto* k : { &namInputKnob, &namOutputKnob })
        addChildComponent (k);

    loadButton.setTooltip ("Load a pedal capture (.nam). Or drop one on the WASP panel");
    loadButton.onClick = [this]
    {
        const auto cur = processor.getNamModelFile (true);
        chooser = std::make_unique<juce::FileChooser> ("Load a pedal capture", cur.existsAsFile() ? cur.getParentDirectory()
                                                                                              : juce::File::getSpecialLocation (juce::File::userHomeDirectory), "*.nam");
        juce::Component::SafePointer<WaspSection> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe] (const juce::FileChooser& fc)
                              {
                                  if (safe != nullptr && fc.getResult().existsAsFile())
                                      safe->loadNam (fc.getResult());
                              });
    };
    toneButton.setTooltip ("TONE3000: pick a pedal capture in your browser - it downloads and loads here");
    toneButton.onClick = [this] { tone3000Menu (processor, toneButton, Tone3000::Target::pedal); };
    clearButton.setTooltip ("Forget the pedal capture");
    clearButton.onClick = [this] { processor.clearNamModel (true); message.clear(); };
    prevButton.setTooltip ("Previous pedal capture in the same folder");
    nextButton.setTooltip ("Next pedal capture in the same folder");
    prevButton.onClick = [this] { processor.stepNamModel (-1, true); };
    nextButton.onClick = [this] { processor.stepNamModel (1, true); };
    toggle (liteToggle, drvNamLite, "A2 captures hold two sizes of the same model: Full (best) and Lite (a fraction of the CPU)");
    for (juce::Component* c : { (juce::Component*) &loadButton, (juce::Component*) &toneButton, (juce::Component*) &clearButton,
                                (juce::Component*) &prevButton, (juce::Component*) &nextButton, (juce::Component*) &liteToggle })
        addChildComponent (c);
}

DriveBlock::Settings WaspSection::current() const
{
    auto get = [this] (const char* id) { return state.getRawParameterValue (id)->load(); };
    DriveBlock::Settings s;
    s.on = get (ParamIDs::drvOn) > 0.5f;
    s.volume = get (ParamIDs::drvVolume) * 0.1f;
    s.drive = get (ParamIDs::drvDrive) * 0.1f;
    s.bright = get (ParamIDs::drvBright) * 0.1f;
    s.attack = get (ParamIDs::drvAttack) * 0.1f;
    s.gate = get (ParamIDs::drvGate) * 0.01f;
    s.character = (int) get (ParamIDs::drvCharacter);
    s.nam = get (ParamIDs::drvNam) > 0.5f;
    s.namInput = get (ParamIDs::drvNamInput) * 0.1f;
    s.namOutput = get (ParamIDs::drvNamOutput) * 0.1f;
    return s;
}

void WaspSection::layoutPage()
{
    PageLayout::placeRight (titleRow(), { { &modeSelector, 150 }, { &characterSelector, 290 } });
    auto hero = heroArea().toFloat();
    cardArea = hero;
    clipArea = hero.removeFromRight (juce::jmin (300.0f, hero.getWidth() * 0.32f));
    hero.removeFromRight (10.0f);
    responseArea = hero;

    // DRIVE and VOLUME large, the voicing small; NAM: INPUT / OUTPUT large, GATE
    if (namMode)
        setStrip ({ { {}, { { &namInputKnob, true }, { &namOutputKnob, true } } }, { {}, { { &gateKnob, false } } } });
    else
        setStrip ({ { {}, { { &driveKnob, true }, { &volumeKnob, true } } }, { {}, { { &brightKnob, false }, { &attackKnob, false }, { &gateKnob, false } } } });

    auto buttons = cardArea.reduced (14.0f, 0.0f).removeFromBottom (44.0f).withTrimmedBottom (10.0f).toNearestInt();
    loadButton.setBounds (buttons.removeFromLeft (130));
    buttons.removeFromLeft (8);
    toneButton.setBounds (buttons.removeFromLeft (120));
    buttons.removeFromLeft (8);
    clearButton.setBounds (buttons.removeFromLeft (80));
    nextButton.setBounds ((int) cardArea.getRight() - 14 - 26, (int) cardArea.getY() + 10, 22, 20);
    prevButton.setBounds (nextButton.getX() - 24, (int) cardArea.getY() + 10, 22, 20);
    liteToggle.setBounds (prevButton.getX() - 8 - 56, (int) cardArea.getY() + 9, 56, 22);
}

void WaspSection::updateVisibility()
{
    for (auto* k : { &volumeKnob, &driveKnob, &brightKnob, &attackKnob })
        k->setVisible (! namMode);
    characterSelector.setVisible (! namMode);
    for (auto* k : { &namInputKnob, &namOutputKnob })
        k->setVisible (namMode);
    for (auto* b : { &loadButton, &toneButton, &clearButton })
        b->setVisible (namMode);
    clearButton.setEnabled (description.isNotEmpty());
    prevButton.setVisible (namMode && description.isNotEmpty());
    nextButton.setVisible (namMode && description.isNotEmpty());
    liteToggle.setVisible (namMode && description.contains (" A2,"));
}

bool WaspSection::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
        if (juce::File (f).hasFileExtension ("nam"))
            return true;
    return false;
}

void WaspSection::filesDropped (const juce::StringArray& files, int, int)
{
    dragOver = false;
    for (const auto& f : files)
        if (juce::File (f).hasFileExtension ("nam"))
        {
            loadNam (juce::File (f));
            break;
        }
    repaint();
}

void WaspSection::loadNam (const juce::File& file)
{
    message = processor.loadNamModel (file, true);
    messageTicks = message.isNotEmpty() ? 150 : 0;
    if (message.isEmpty())
        for (auto id : { ParamIDs::drvNam, ParamIDs::drvOn })   // loading a capture means you want to hear it
            if (auto* param = state.getParameter (id))
            {
                param->beginChangeGesture();
                param->setValueNotifyingHost (1.0f);
                param->endChangeGesture();
            }
    repaint();
}

void WaspSection::paintPage (juce::Graphics& g)
{
    const auto s = current();
    if (s.nam)
    {
        drawInset (g, cardArea, 6.0f);
        g.setColour (dragOver ? Colours::accentBright : Colours::panelBorder);
        g.drawRoundedRectangle (cardArea, 6.0f, dragOver ? 2.0f : 1.0f);
        auto t = cardArea.reduced (14.0f, 10.0f);
        g.setFont (font (15.0f, true));
        g.setColour (description.isNotEmpty() ? Colours::text : Colours::textDim);
        g.drawFittedText (description.isNotEmpty() ? description : juce::String ("no pedal capture loaded"),
                          t.removeFromTop (22.0f).withTrimmedRight (126.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
        g.setFont (font (12.5f));
        g.setColour (message.isNotEmpty() ? Colours::ledRed : (toneStatus.isNotEmpty() ? Colours::accent : Colours::textFaint));
        g.drawFittedText (message.isNotEmpty() ? message : toneStatus.isNotEmpty() ? toneStatus
                              : juce::String ("Drop a pedal .nam here or find one on TONE3000. INPUT and OUTPUT at 5 = the pedal as captured."),
                          t.removeFromTop (36.0f).toNearestInt(), juce::Justification::topLeft, 2, 0.85f);
        return;
    }
    const auto curveColour = Colours::accent.withAlpha (s.on ? 0.95f : 0.4f);
    for (auto a : { responseArea, clipArea })
    {
        drawInset (g, a, 5.0f);
        g.setColour (Colours::panelBorder);
        g.drawRoundedRectangle (a, 5.0f, 1.0f);
    }
    g.setFont (font (11.5f, true));
    g.setColour (Colours::textFaint);

    // frequency response (small signal), 30 Hz .. 12 kHz, -30 .. +30 dB
    {
        const auto a = responseArea.reduced (6.0f, 8.0f);
        auto xFor = [a] (double hz) { return a.getX() + a.getWidth() * (float) (std::log (hz / 30.0) / std::log (12000.0 / 30.0)); };
        auto yFor = [a] (float db) { return a.getY() + a.getHeight() * (30.0f - juce::jlimit (-30.0f, 30.0f, db)) / 60.0f; };
        g.setColour (Colours::panelBorder.withAlpha (0.6f));
        for (double hz : { 100.0, 1000.0, 10000.0 })
            g.fillRect (juce::Rectangle<float> (xFor (hz), a.getY(), 1.0f, a.getHeight()));
        g.fillRect (juce::Rectangle<float> (a.getX(), yFor (0.0f), a.getWidth(), 1.0f));
        juce::Path p;
        for (int i = 0; i <= 90; ++i)
        {
            const double hz = 30.0 * std::pow (12000.0 / 30.0, i / 90.0);
            const float x = xFor (hz), y = yFor (DriveBlock::responseDb (s, hz) + DriveBlock::volumeDb (s.volume));
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        g.setColour (Ink::ink);
        g.strokePath (p, juce::PathStrokeType (5.0f));
        g.setColour (curveColour);
        g.strokePath (p, juce::PathStrokeType (1.8f));
        g.setColour (Colours::textFaint);
        g.drawText ("100", juce::Rectangle<float> (xFor (100.0) + 3.0f, a.getBottom() - 14.0f, 30.0f, 14.0f), juce::Justification::centredLeft, false);
        g.drawText ("1k", juce::Rectangle<float> (xFor (1000.0) + 3.0f, a.getBottom() - 14.0f, 30.0f, 14.0f), juce::Justification::centredLeft, false);
        g.drawText ("10k", juce::Rectangle<float> (xFor (10000.0) + 3.0f, a.getBottom() - 14.0f, 30.0f, 14.0f), juce::Justification::centredLeft, false);
        g.drawText ("RESPONSE", a.withHeight (14.0f), juce::Justification::topLeft, false);
    }

    // clipping curve: output vs input over a hot guitar's range (peaks up to -6 dBFS), scaled to fit;
    // the straight line is a clean boost for reference
    {
        const auto a = clipArea.reduced (8.0f, 8.0f);
        const float range = 0.5f;
        const float volts = DriveBlock::kVolts * juce::Decibels::decibelsToGain (DriveBlock::tuneFor (s.character).inDb);
        std::array<float, 81> ys {};
        float peak = 1.0e-6f;
        for (int i = 0; i <= 80; ++i)
        {
            ys[(size_t) i] = DriveBlock::transferVolts (s.drive, (-range + 2.0f * range * (float) i / 80.0f) * volts, s.character);
            peak = juce::jmax (peak, std::abs (ys[(size_t) i]));
        }
        auto xFor = [a, range] (float v) { return a.getCentreX() + a.getWidth() * 0.5f * v / range; };
        auto yFor = [a, peak] (float v) { return a.getCentreY() - a.getHeight() * 0.46f * v / peak; };
        g.setColour (Colours::panelBorder.withAlpha (0.6f));
        g.fillRect (juce::Rectangle<float> (a.getCentreX(), a.getY(), 1.0f, a.getHeight()));
        g.fillRect (juce::Rectangle<float> (a.getX(), a.getCentreY(), a.getWidth(), 1.0f));
        juce::Path dry, p;
        dry.startNewSubPath (xFor (-range), a.getCentreY() + a.getHeight() * 0.46f);
        dry.lineTo (xFor (range), a.getCentreY() - a.getHeight() * 0.46f);
        g.strokePath (dry, juce::PathStrokeType (1.0f));
        for (int i = 0; i <= 80; ++i)
        {
            const float x = xFor (-range + 2.0f * range * (float) i / 80.0f), y = yFor (ys[(size_t) i]);
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        g.setColour (Ink::ink);
        g.strokePath (p, juce::PathStrokeType (5.0f));
        g.setColour (curveColour);
        g.strokePath (p, juce::PathStrokeType (1.8f));
        // live: where the playing sits on the curve now (both swings of the wave)
        if (liveLevel > 0.01f && s.on)
            for (float sign : { 1.0f, -1.0f })
            {
                const float lx = sign * juce::jmin (range, liveLevel * 1.0f);
                const juce::Point<float> d (xFor (lx), yFor (DriveBlock::transferVolts (s.drive, lx * volts, s.character)));
                Ink::glow (g, d, 9.0f, 0.9f);
                g.setColour (Ink::ink);
                g.fillEllipse (juce::Rectangle<float> (10.0f, 10.0f).withCentre (d.translated (1.0f, 1.5f)));
                g.setColour (Colours::accentBright);
                g.fillEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre (d));
                g.setColour (Ink::ink);
                g.drawEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre (d), 1.6f);
            }
        g.setColour (Colours::textFaint);
        g.drawText ("CLIPPING", a.withHeight (14.0f), juce::Justification::topLeft, false);
    }
}

void WaspSection::tick()
{
    EffectPage::tick();
    const auto s = current();
    if (const float l = s.on && ! s.nam ? juce::jlimit (0.0f, 2.0f, processor.getUiInputPeak()) : 0.0f; std::abs (l - liveLevel) > 0.004f)
    {
        liveLevel = l;
        repaint (clipArea.toNearestInt().expanded (6));
    }
    bool changed = false;
    if (const auto st = processor.getTone3000Status (Tone3000::Target::pedal); st != toneStatus)
    {
        toneStatus = st;
        changed = true;
    }
    if (messageTicks > 0 && --messageTicks == 0)
    {
        message.clear();
        changed = true;
    }
    if (const auto d = processor.getNamModelDescription (true); d != description)
    {
        description = d;
        changed = true;
    }
    if (changed || ! shownValid || s.on != shown.on || s.volume != shown.volume || s.drive != shown.drive || s.bright != shown.bright
        || s.attack != shown.attack || s.character != shown.character || s.nam != shown.nam)
    {
        shown = s;
        shownValid = true;
        const bool relayout = namMode != s.nam;
        namMode = s.nam;
        for (auto* k : { &volumeKnob, &driveKnob, &brightKnob, &attackKnob, &gateKnob, &namInputKnob, &namOutputKnob })
            k->setAlpha (s.on ? 1.0f : 0.38f);
        updateVisibility();
        if (relayout)
            resized();
        repaint();
    }
}
