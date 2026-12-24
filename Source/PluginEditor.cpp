#include "PluginEditor.h"
#include "Version.h"
#include "StandaloneApp.h"
#include "GUI/ArtCache.h"
#include "GUI/Ink.h"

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
MainPanel::MainPanel (SwarmnessAudioProcessor& p)
    : processor (p),
      state (p.getAPVTS()),
      chainStrip (p.getAPVTS()),
      eqPage (p),
      reverbPage (p),
      delayPage (p),
      modPage (p),
      cabSection (p),
      wasp (p),
      ampCab (p),
      honeyView (p),
      smokeView (p),
      shiftView (p),
      hiveView (p),
      wingsView (p),
      presetBar (p.getPresetManager()),
      tunerOverlay (p.getTuner()),
      autoPanel (p),
      switchModeSelector (param (state, ParamIDs::switchMode), { "MOMENTARY", "LATCH" }),
      licencePanel (p),
      oct1Switch   (param (state, ParamIDs::oct1),      "SHIFT A", Colours::accent,  false, [this] { return footswitchesMomentary(); }),
      oct2Switch   (param (state, ParamIDs::oct2),      "SHIFT B", Colours::accent,  false, [this] { return footswitchesMomentary(); }),
      magicSwitch  (param (state, ParamIDs::magicHold), "VENOM",  juce::Colour (0xffb46bff), false, [this] { return footswitchesMomentary(); }),
      stingSwitch  (param (state, ParamIDs::stingHold), "STING",  juce::Colour (0xff5fd36b), false, [this] { return footswitchesMomentary(); }),
      bypassSwitch (param (state, ParamIDs::bypass),    "ON",     Colours::ledRed,  true,  nullptr),
      loopButton   (param (state, ParamIDs::outLoop))
{
    using namespace ParamIDs;


    backdrop.painter = [this] (juce::Graphics& g) { paintBackdrop (g); };
    backdrop.setInterceptsMouseClicks (false, false);
    backdrop.setBufferedToImage (true);
    backdrop.setOpaque (true);
    addAndMakeVisible (backdrop);

    // Pages
    addChildComponent (wasp);
    addChildComponent (ampCab);
    addChildComponent (eqPage);
    addChildComponent (reverbPage);
    addChildComponent (delayPage);
    addChildComponent (modPage);
    addChildComponent (cabSection);
    addChildComponent (honeyView);
    addChildComponent (smokeView);
    addChildComponent (shiftView);
    addChildComponent (hiveView);
    addChildComponent (wingsView);

    // Chain strip
    chainStrip.getLayout = [this] { return processor.getRequestedLayout(); };
    chainStrip.setLayout = [this] (const Chain::Layout& l) { processor.setChainLayout (l); };
    chainStrip.onBlockClicked = [this] (int block)
    {
        if (mini)
            setMini (false);   // a tile opens the full view at its page
        showPage (pageForBlock (block));
    };
    chainStrip.onBlockRightClick = [this] (int block)
    {
        if (auto* id = ChainStrip::powerParamFor (block))
            showMidiMenu (id, &chainStrip, -1, block);
    };
    chainStrip.isBlockActive = [this] (int block)
    {
        return (block == Chain::shift && processor.getMeters().noiseEngaged.load()) || blockEngaged (block);
    };
    // the tiles' second line: what the block is set to, where one word says it
    chainStrip.subtitleFor = [this] (int block) -> juce::String
    {
        using namespace ParamIDs;
        auto index = [this] (const char* id) { return juce::roundToInt (state.getRawParameterValue (id)->load()); };
        auto pick = [] (const juce::StringArray& names, int i) { return names[juce::jlimit (0, names.size() - 1, i)].toUpperCase(); };
        switch (block)
        {
            case Chain::amp:
            case Chain::cab:
            {
                // with DUAL: both rigs, "BRIT + STEEL"
                auto one = [&] (int rig)
                {
                    if (block == Chain::cab)
                        return pick (ParamChoices::cabTypes, index (ParamIDs::cabIdsFor (rig).type));
                    const int ch = index (ParamIDs::ampIdsFor (rig).channel);
                    return ch >= 3 ? juce::String ("NAM") : juce::String (AmpBlock::channelModel (ch));
                };
                return paramOn (rigDual) ? one (0) + " + " + one (1) : one (0);
            }
            case Chain::drive: return paramOn (drvNam) ? juce::String ("NAM") : pick (ParamChoices::waspCharacters, index (drvCharacter));
            case Chain::crypt: return pick (ParamChoices::reverbTypes, index (revType));
            case Chain::haunt:
                return pick (ParamChoices::hauntModes, index (dlMode)) + " "
                       + (paramOn (dlSync) ? ParamChoices::divisions[juce::jlimit (0, ParamChoices::divisions.size() - 1, index (dlDiv))]
                                           : juce::String (index (dlTime)) + "MS");
            case Chain::smoke: return pick (ParamChoices::fuzzCircuits, index (fuzzCircuit)) + " " + pick (ParamChoices::fuzzVoices, index (fuzzVoice));
            case Chain::wings:
            {
                const auto m = pick (ParamChoices::wingsModes, index (wgMode));
                return paramOn (flowSync) ? m + " " + ParamChoices::divisions[juce::jlimit (0, ParamChoices::divisions.size() - 1, index (flowDiv))] : m;
            }
            case Chain::swarm:
            {
                const int mode = index (swarmMode);
                if (mode == ModEngine::rotary)
                    return paramOn (swarmDeep) ? "ROTARY FAST" : "ROTARY SLOW";
                if (paramOn (swarmSync))
                    return pick (ParamChoices::swarmModes, mode) + " " + ParamChoices::swarmDivisions[juce::jlimit (0, ParamChoices::swarmDivisions.size() - 1, index (swarmDiv))].toUpperCase();
                return pick (ParamChoices::swarmModes, mode);
            }
            case Chain::shift:
            {
                auto st = [] (int v) { return (v > 0 ? "+" : "") + juce::String (v); };
                return st (index (shiftA)) + " / " + st (index (shiftB));
            }
            default:           return {};
        }
    };
    chainStrip.stompMarksFor = [this] (int block)
    {
        using namespace ParamIDs;
        auto wired = [this] (const char* id) { return id != nullptr && state.getRawParameterValue (id)->load() > 0.5f; };
        if (block == Chain::shift)
            return (wired (linkOct1) || wired (linkOct2) ? 1 : 0) | (wired (stingShiftA) || wired (stingShiftB) ? 2 : 0);
        return (wired (venomBlock[block]) ? 1 : 0) | (wired (stingBlock[block]) ? 2 : 0);
    };
    addAndMakeVisible (chainStrip);
    mascot.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (mascot);   // over the chain, under the pages and every overlay

    addAndMakeVisible (presetBar);
    addAndMakeVisible (switchModeSelector);
    switchModeSelector.setComponentID ("switchMode");
    switchModeSelector.setTooltip ("Footswitches: MOMENTARY = active only while held, LATCH = click on / click off");
    addAndMakeVisible (infoButton);
    infoButton.setTooltip ("? = help mode: tap any knob, switch, picture or a page's title to see what it does. ? again (or Esc) to leave");
    infoButton.setComponentID ("helpButton");
    infoButton.onClick = [this]
    {
        const bool on = ! helpOverlay.isActive();
        helpOverlay.setActive (on);
        infoButton.setToggleState (on, juce::dontSendNotification);
    };
    helpOverlay.onClosed = [this] { infoButton.setToggleState (false, juce::dontSendNotification); };
    addAndMakeVisible (miniButton);
    miniButton.setTooltip ("PLAY: a small window with just the chain, the scenes and the footswitches - for playing live. FULL brings the pages back");
    miniButton.onClick = [this] { setMini (! mini); };

    // Scenes
    auto& pm = processor.getPresetManager();
    sceneBar.getCurrent = [&pm] { return pm.getCurrentScene(); };
    sceneBar.isUsed = [&pm] (int k) { return pm.isSceneUsed (k); };
    sceneBar.describeMidi = [this] (int k) { return processor.describeMidiBinding (ParamIDs::scene, k); };
    sceneBar.onSelect = [this] (int k)
    {
        if (auto* p = state.getParameter (ParamIDs::scene))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->convertTo0to1 ((float) k));
            p->endChangeGesture();
        }
    };
    sceneBar.onRightClick = [this] (int k) { showMidiMenu (ParamIDs::scene, &sceneBar, k); };
    sceneBar.nameFor = [&pm] (int k) { return pm.getSceneName (k); };
    sceneBar.onRename = [this] (int k) { renameScene (k); };
    sceneBar.setTooltip ("SCENES: four versions of the preset's sound. Click = switch, double-click = name it (VERSE, BREAKDOWN, LEAD...), "
                         "right-click = MIDI learn, copy, rename");
    addAndMakeVisible (sceneBar);

    // OUTPUT
    inputKnob .attach (state, input,  "INPUT: input gain - how hard SMOKE, WASP, the AMP and the pitch tracking are hit. Aim for peaks in the green zone of the IN meter");
    addAndMakeVisible (inputKnob);
    inMeter.setTargetZone (-12.0f, -2.0f);
    inMeter.setTooltip ("Input level after INPUT - aim for peaks in the green zone");
    learnButton.setTooltip ("LEARN: play hard for 5 seconds - INPUT is set to the level the presets are made for");
    learnButton.onClick = [this] { processor.startInputLearn(); };
    addAndMakeVisible (learnButton);
    attachButton (*this, outFreezeToggle, outFreeze, "FREEZE: holds what is sounding right now as a pad (the whole output) while you play on top. "
                                                     "Let go, the pad fades over its RELEASE (2 s by default). Wire VENOM or STING to it for a pedal. "
                                                     "Right-click: the RELEASE time, MIDI learn");
    loopButton.setTooltip ("LOOP: a looper at the end of the chain. Tap = record; tap = the loop closes and plays (while HIVE's repeats sound, "
                           "on a whole number of its steps, so the pattern keeps its time); tap = overdub, tap = play again. Double tap = stop "
                           "(a tap plays it from the start); hold 1 s = clear. It keeps playing whatever you switch - blocks, scenes, the "
                           "plug-in off. Up to 40 s. Right-click: MIDI learn a pedal; VENOM / STING can be its button (their right-click menus)");
    addAndMakeVisible (loopButton);
    attachButton (*this, outStopToggle, outStop, "STOP: a tape stop of everything - the output slows to a halt (pitch falls) and spins back up when released "
                                                 "(Output Stop Time, 1 s by default, is an automatable parameter). Right-click: MIDI learn");
    volumeKnob.attach (state, output, "Output level");
    addAndMakeVisible (volumeKnob);
    inGateKnob.attach (state, inGate, "GATE: one noise gate for the whole chain, right after INPUT, keyed from your guitar (0 = off, then -75 .. -20 dBFS). "
                                      "Opens on the pick a moment early, holds 30 ms, lets a note's tail fade instead of chopping it; shuts fast after a mute");
    addAndMakeVisible (inGateKnob);

    // Footswitches
    oct1Switch  .setTooltip ("SHIFT A: transposes by the SHIFT A interval (hold, or click in LATCH mode) - works even while the plug-in is bypassed. Right-click: MIDI learn");
    oct2Switch  .setTooltip ("SHIFT B: transposes by the SHIFT B interval (wins over A, or adds to it with STACK) - works even while the plug-in is bypassed. Right-click: MIDI learn");
    magicSwitch .setTooltip ("VENOM: a stomp - while held it engages what you wire to it (right-click: per scene). Out of the box: HIVE on and its trails slammed "
                             "into self-oscillation; the LINK switches bring SHIFT A / B along. Works even with the block or the plug-in off. Right-click: wiring, MIDI learn");
    stingSwitch .setTooltip ("STING: a second stomp - right-click to choose, per scene, which blocks it switches on or off while held (a solo boost, a clean drop, "
                             "a freeze...). Works even with the plug-in off. Right-click: wiring, MIDI learn");
    bypassSwitch.setTooltip ("Plug-in on / bypass. The SHIFT, VENOM and STING footswitches still work while bypassed, like momentary pedals. Right-click: MIDI learn");
    attachButton (*this, link1Switch, linkOct1, "LINK: pressing VENOM also engages SHIFT A");
    attachButton (*this, link2Switch, linkOct2, "LINK: pressing VENOM also engages SHIFT B");
    for (auto* c : std::initializer_list<juce::Component*> { &oct1Switch, &oct2Switch, &magicSwitch, &stingSwitch, &bypassSwitch, &inMeter, &outMeter })
        addAndMakeVisible (c);

    learnMarker.setInterceptsMouseClicks (false, false);
    addChildComponent (learnMarker);
    addMouseListener (this, true);   // right-clicks anywhere -> MIDI menu of the control under the mouse

    addChildComponent (helpOverlay);
    addChildComponent (licencePanel);
    addAndMakeVisible (licenceButton);
    licenceButton.setTooltip ("The licence: a 7-day trial, then a key from the store. Click to activate");
    licenceButton.onClick = [this] { licencePanel.refresh(); licencePanel.setVisible (true); licencePanel.toFront (false); };
    processor.getLicence().onChange = [this] { refreshLicence(); };
    refreshLicence();
    if (! processor.getLicence().isAuthorised())
    {
        licencePanel.refresh();
        licencePanel.setVisible (true);
        licencePanel.toFront (false);
    }
    addChildComponent (tunerOverlay);
    for (auto* b : { &undoButton, &redoButton })
    {
        addAndMakeVisible (b);
        b->setEnabled (false);
    }
    undoButton.setComponentID ("undoButton");
    redoButton.setComponentID ("redoButton");
    undoButton.onClick = [this] { processor.getUndo().undo(); tick(); };
    redoButton.onClick = [this] { processor.getUndo().redo(); tick(); };
    addAndMakeVisible (tunerButton);
    tunerButton.setTooltip ("TUNE: open the tuner (MUTE silences the output while it is open)");
    tunerButton.onClick = [this] { tunerOverlay.open(); };
    addChildComponent (autoPanel);
    addAndMakeVisible (autoButton);
    autoButton.setClickingTogglesState (false);
    autoButton.setTooltip ("AUTO: a pattern that presses the footswitches for you - all the time, once per pick, or while you hold one. "
                           "Click: its panel; lit = on. Right-click: on / off, MIDI learn");
    MidiLearnable::tag (autoButton, ParamIDs::atOn);
    autoButton.onClick = [this] { if (autoPanel.isVisible()) autoPanel.close(); else autoPanel.open(); };

    Knob::alwaysShowValues = processor.getUiValues();
    presetBar.extraMenuItems = [this] (juce::PopupMenu& m)   // (the menu goes when the bar does)
    {
        m.addItem ("Compact window (phones, small screens)", true, compact, [this] { setCompact (! compact); });
        m.addItem ("Always show knob values", true, Knob::alwaysShowValues, [this]
        {
            Knob::alwaysShowValues = ! Knob::alwaysShowValues;
            processor.setUiValues (Knob::alwaysShowValues);
            repaint();
        });
       #if JucePlugin_Build_Standalone
        if (processor.wrapperType == juce::AudioProcessor::wrapperType_Standalone)
        {
            m.addSeparator();
            m.addItem ("Audio/MIDI settings (input channel, input source)...", [] { StandaloneShell::showAudioSettings(); });
        }
       #endif
        m.addSeparator();
        m.addItem ("Support Swarmness (Boosty)...", [] { juce::URL (SWARMNESS_SUPPORT_URL).launchInDefaultBrowser(); });
    };
    // the LINK switches left the footer: VENOM's wiring menu has SHIFT A / B (the parameters are unchanged)
    link1Switch.setVisible (false);
    link2Switch.setVisible (false);

    addChildComponent (playEditTabs);
    playEditTabs.setTooltip ("PLAY: the scenes and the stomps, large - for playing. EDIT: the chain and a block's page");
    playEditTabs.onSelect = [this] (int i) { setMini (i == 0); };

    mini = processor.getUiMini();
    compact = processor.getUiCompact();
    playEditTabs.setSelectedIndex (mini ? 0 : 1);
    setSize (getBaseWidth(), getBaseHeight());
    showPage (processor.getUiPage());
    tick();
}

MainPanel::~MainPanel()
{
    processor.getLicence().onChange = nullptr;   // no more callbacks into a panel that is gone
    processor.getUndo().forgetOpenGestures();
}


void MainPanel::attachButton (juce::Component& parent, juce::Button& b, const juce::String& id, const juce::String& tooltip)
{
    parent.addAndMakeVisible (b);
    b.setTooltip (tooltip);
    MidiLearnable::tag (b, id);
    buttonAttachments.push_back (std::make_unique<APVTS::ButtonAttachment> (state, id, b));
}

int MainPanel::pageForBlock (int block)
{
    switch (block)
    {
        case Chain::honey: return honeyPage;
        case Chain::smoke: return smokePage;
        case Chain::shift: return shiftPage;
        case Chain::pitch: return hivePage;
        case Chain::drive: return waspPage;
        case Chain::amp:   return rigPage;
        case Chain::cab:   return cabPage;
        case Chain::swarm: return swarmPage;
        case Chain::wings: return wingsPage;
        case Chain::comb:  return combPage;
        case Chain::carve: return carvePage;
        case Chain::crypt: return cryptPage;
        case Chain::haunt: return hauntPage;
        default:           return rigPage;
    }
}

void MainPanel::setMini (bool shouldBeMini)
{
    if (shouldBeMini == mini)
        return;
    mini = shouldBeMini;
    processor.setUiMini (mini);
    playEditTabs.setSelectedIndex (mini ? 0 : 1);
    setSize (getBaseWidth(), getBaseHeight());
    resized();   // the compact window keeps its size: its tabs still swap what shows
    showPage (currentPage);
    if (onModeChanged != nullptr)
        onModeChanged();
}

void MainPanel::setCompact (bool shouldBeCompact)
{
    if (shouldBeCompact == compact)
        return;
    compact = shouldBeCompact;
    processor.setUiCompact (compact);
    playEditTabs.setSelectedIndex (mini ? 0 : 1);
    setSize (getBaseWidth(), getBaseHeight());
    resized();
    showPage (currentPage);
    backdrop.repaint();
    if (onModeChanged != nullptr)
        onModeChanged();
}

void MainPanel::updateModeVisibility()
{
    const bool deck = ! compact || mini;
    for (auto* c : std::initializer_list<juce::Component*> { &oct1Switch, &oct2Switch, &magicSwitch, &stingSwitch, &bypassSwitch, &sceneBar,
                                                             &switchModeSelector, &autoButton, &inMeter, &outMeter, &volumeKnob, &outFreezeToggle, &outStopToggle, &loopButton })
        c->setVisible (deck);
    for (auto* c : std::initializer_list<juce::Component*> { &inputKnob, &inGateKnob, &learnButton, &miniButton })
        c->setVisible (! compact);
    playEditTabs.setVisible (compact);
    chainStrip.setVisible (! compact || ! mini);
}

void MainPanel::showPage (int page)
{
    currentPage = page < 0 || page >= numPages ? (int) rigPage : page;
    autoPanel.close();   // (it lies over the page)
    processor.setUiPage (currentPage);
    wasp.setVisible (! mini && currentPage == waspPage);
    ampCab.setVisible (! mini && currentPage == rigPage);
    eqPage.setView (currentPage == carvePage ? 1 : 0);
    eqPage.setVisible (! mini && (currentPage == combPage || currentPage == carvePage));
    reverbPage.setVisible (! mini && currentPage == cryptPage);
    delayPage.setVisible (! mini && currentPage == hauntPage);
    modPage.setVisible (! mini && currentPage == swarmPage);
    cabSection.setVisible (! mini && currentPage == cabPage);
    honeyView.setVisible (! mini && currentPage == honeyPage);
    smokeView.setVisible (! mini && currentPage == smokePage);
    shiftView.setVisible (! mini && currentPage == shiftPage);
    hiveView.setVisible (! mini && currentPage == hivePage);
    wingsView.setVisible (! mini && currentPage == wingsPage);
    miniButton.setToggleState (mini, juce::dontSendNotification);
    miniButton.setButtonText (mini ? "FULL" : "PLAY");
    if (! eqPage.isVisible())
        processor.getSpectrumTap().setActive (false);

    std::array<bool, Chain::numBlocks> hi {};
    for (int b = 0; b < Chain::numBlocks; ++b)
        hi[(size_t) b] = ! mini && pageShowsBlock (currentPage, b);   // PLAY shows no page: nothing to point at
    chainStrip.setHighlighted (hi);
    backdrop.repaint();
}

bool MainPanel::paramOn (const char* id) const
{
    return state.getRawParameterValue (id)->load() > 0.5f;
}

bool MainPanel::footswitchesMomentary() const
{
    return state.getRawParameterValue (ParamIDs::switchMode)->load() < 0.5f;
}

//==============================================================================
void MainPanel::resized()
{
    updateModeVisibility();
    helpOverlay.setBounds (getLocalBounds());
    licencePanel.setBounds (getLocalBounds());
    tunerOverlay.setBounds (getLocalBounds());
    backdrop.setBounds (getLocalBounds());
    placeAutoPanel();
    inMeter.setCaptionAbove (! compact);    // the deck letters IN / OUT like its knobs; the compact bottom row keeps them at the side
    outMeter.setCaptionAbove (! compact);
    if (compact)
    {
        layoutCompact();
        return;
    }
    chainStrip.setTransform ({});
    for (auto* c : std::initializer_list<juce::Component*> { &eqPage, &reverbPage, &delayPage, &modPage, &cabSection, &wasp, &ampCab,
                                                             &honeyView, &smokeView, &shiftView, &hiveView, &wingsView })
        c->setTransform ({});

    // Header
    presetBar.setBounds (300, 16, 480, 32);
    undoButton.setBounds (790, 16, 44, 32);
    redoButton.setBounds (840, 16, 44, 32);
    tunerButton.setBounds (902, 16, 56, 32);
    miniButton.setBounds (964, 16, 76, 32);
    infoButton.setBounds (baseWidth - 16 - 32, 16, 32, 32);

    // Chain strip (tiles + the PRE / RIG / POST band) and the page area below it: one block at a time.
    // The chain is the navigation, so it gets the room; a page keeps its knobs together in the middle.
    chainStrip.setBounds (16, 70, baseWidth - 32, 60 + (int) ChainStrip::zoneBandHeight);
    pageArea = pageBounds();
    for (auto* c : std::initializer_list<juce::Component*> { &eqPage, &reverbPage, &delayPage, &modPage, &cabSection, &wasp, &ampCab,
                                                             &honeyView, &smokeView, &shiftView, &hiveView, &wingsView })
        c->setBounds (pageArea);

    // The deck: one plate with the scenes (and MOMENTARY / LATCH) over the footswitches; levels and meters at the sides
    {
        const int plateY = mini ? 154 : 482, plateW = 628;
        footswitchArea = juce::Rectangle<float> ((float) (baseWidth - plateW) * 0.5f, (float) plateY, (float) plateW, 146.0f);
        const auto plate = footswitchArea.toNearestInt();
        sceneBar.setBounds (plate.getX() + 10, plate.getY() + 8, 374, 30);
        autoButton.setBounds (sceneBar.getRight() + 6, plate.getY() + 11, 66, 24);
        switchModeSelector.setBounds (plate.getRight() - 14 - 150, plate.getY() + 11, 150, 24);
        const int fy = plate.getY() + 38, fw = 92, fh = 104, spacing = 120;
        int x = plate.getCentreX() - (spacing * 4 + fw) / 2;
        for (auto* f : { &oct1Switch, &oct2Switch, &magicSwitch, &stingSwitch, &bypassSwitch })
        {
            f->setBounds (x, fy, fw, fh);
            x += spacing;
        }
        link1Switch.setBounds (oct1Switch.getRight() + 2, fy + 34, 38, 50);
        link2Switch.setBounds (oct2Switch.getRight() + 2, fy + 34, 38, 50);
        // the two sides mirror each other: INPUT, GATE, IN | OUT, VOLUME. Every caption on one line, the meters' bars
        // on the dials' centre line, LEARN / FREEZE / STOP on one row under the meters, level with the knobs' bottoms
        const int ly = plate.getY() + 16, margin = 14, toPlate = 10, knobW = 66, knobH = 100, rowH = 18, rowY = ly + knobH - rowH;
        inputKnob .setBounds (margin, ly, knobW, knobH);
        inGateKnob.setBounds (margin + knobW + 2, ly, knobW, knobH);
        volumeKnob.setBounds (baseWidth - margin - knobW, ly, knobW, knobH);
        const int inX = inGateKnob.getRight() + 8, inRight = plate.getX() - toPlate;
        const int outX = baseWidth - inRight, outRight = volumeKnob.getX() - 8;
        inMeter .setBounds (inX, ly, inRight - inX, rowY - ly);
        outMeter.setBounds (outX, ly, outRight - outX, rowY - ly);
        learnButton.setBounds (inX, rowY, inRight - inX, rowH);
        const int half = (outRight - outX - 8) / 2;
        outFreezeToggle.setBounds (outX, rowY, half, rowH);
        outStopToggle  .setBounds (outRight - half, rowY, half, rowH);
        loopButton.setBounds (outX, rowY + rowH + 6, outRight - outX, rowH + 4);
    }

    licenceButton.setBounds (76, getBaseHeight() - 25, 170, 20);
}

void MainPanel::placeAutoPanel()
{
    // over the page in the full view (the deck stays free); in the middle of the smaller windows
    const auto room = compact || mini ? getLocalBounds() : pageBounds();
    autoPanel.setBounds (room.withSizeKeepingCentre (AutoPanel::width, juce::jmin (AutoPanel::height, room.getHeight() - 4)));
}

void MainPanel::layoutCompact()
{
    // the top row: PLAY | EDIT, the preset, TUNE, ?
    playEditTabs.setBounds (12, 10, 150, 32);
    presetBar.setBounds (172, 10, 470, 32);
    undoButton.setBounds (648, 10, 34, 32);
    redoButton.setBounds (686, 10, 34, 32);
    tunerButton.setBounds (724, 10, 64, 32);
    infoButton.setBounds (compactWidth - 12 - 32, 10, 32, 32);
    licenceButton.setBounds (12, compactHeight - 24, 170, 20);

    // EDIT: the chain and the page, as in the full view but smaller
    const float s = (float) (compactWidth - 32) / (float) (baseWidth - 32);
    const int chainH = 60 + (int) ChainStrip::zoneBandHeight;
    chainStrip.setBounds (0, 0, baseWidth - 32, chainH);
    chainStrip.setTransform (juce::AffineTransform::scale (s).translated (16.0f, 54.0f));
    const auto page = pageBounds();
    for (auto* c : std::initializer_list<juce::Component*> { &eqPage, &reverbPage, &delayPage, &modPage, &cabSection, &wasp, &ampCab,
                                                             &honeyView, &smokeView, &shiftView, &hiveView, &wingsView })
    {
        c->setBounds (0, 0, page.getWidth(), page.getHeight());
        c->setTransform (juce::AffineTransform::scale (s).translated (16.0f, 54.0f + (float) chainH * s + 6.0f));
    }

    // PLAY: the scenes and the stomps large, VOLUME; MOMENTARY / LATCH, the meters, FREEZE and STOP along the bottom
    sceneBar.setBounds (12, 56, compactWidth - 24 - 96, 46);
    autoButton.setBounds (compactWidth - 12 - 84, 64, 84, 30);
    const int fy = 110, fw = 128, fh = 200, spacing = 136;
    int x = 22;
    for (auto* f : { &oct1Switch, &oct2Switch, &magicSwitch, &stingSwitch, &bypassSwitch })
    {
        f->setBounds (x, fy, fw, fh);
        x += spacing;
    }
    footswitchArea = { 12.0f, (float) fy - 6.0f, (float) (bypassSwitch.getRight() - 12 + 10), (float) fh + 10.0f };
    volumeKnob.setBounds (compactWidth - 12 - 112, fy + 30, 112, 140);
    const int by = compactHeight - 36;
    switchModeSelector.setBounds (12, by, 180, 26);
    inMeter.setBounds (206, by, 130, 26);
    outMeter.setBounds (348, by, 170, 26);
    loopButton.setBounds (compactWidth - 12 - 3 * 86 - 16, by + 2, 86, 22);
    outFreezeToggle.setBounds (compactWidth - 12 - 2 * 86 - 8, by + 2, 86, 22);
    outStopToggle.setBounds (compactWidth - 12 - 86, by + 2, 86, 22);
}

//==============================================================================
void MainPanel::paintBackdrop (juce::Graphics& g)
{
    const float H = (float) getBaseHeight(), W = (float) getBaseWidth();

    // The wall: coal with an orange halftone glow behind the page and the comb in the corners. It changes only
    // with the window's size, scale or mode, so it is drawn once into an image at device resolution.
    const float scale = juce::jmax (0.25f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const juce::String key = juce::String (W, 0) + "x" + juce::String (H, 0) + "@" + juce::String (scale, 2)
                             + (compact ? "c" : "") + (mini ? "m" : "");
    if (key != backdropKey || backdropCache.isNull())
    {
        backdropKey = key;
        backdropCache = juce::Image (juce::Image::ARGB, juce::roundToInt (W * scale), juce::roundToInt (H * scale), true);
        juce::Graphics bg (backdropCache);
        bg.addTransform (juce::AffineTransform::scale (scale));
        bg.fillAll (Ink::coal);
        juce::Path all;
        all.addRectangle (0.0f, 0.0f, W, H);
        Ink::halftone (bg, all, { 0.0f, 0.0f, W, H }, juce::Colour (0xfff07814), 5.2f, [W, H] (juce::Point<float> p)
        {
            const float r = std::hypot ((p.x - W * 0.5f) / (W * 0.62f), (p.y - H * 0.52f) / (H * 0.62f));
            return 0.9f * std::pow (juce::jmax (0.0f, 1.0f - r), 1.4f);
        });
        const auto& corner = ArtCache::get().corner;
        if (corner.isValid())
        {
            const float s = (compact || mini) ? 150.0f : 220.0f, sx = s / (float) corner.getWidth(), sy = s / (float) corner.getHeight();
            bg.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
            bg.setOpacity (0.95f);
            bg.drawImageTransformed (corner, juce::AffineTransform::scale (sx, sy).translated (0.0f, H - s));    // as drawn: bottom left
            bg.drawImageTransformed (corner, juce::AffineTransform::scale (-sx, sy).translated (W, H - s));      // bottom right
            bg.setOpacity (0.75f);
            bg.drawImageTransformed (corner, juce::AffineTransform::scale (sx, -sy).translated (0.0f, s));       // top left
            bg.drawImageTransformed (corner, juce::AffineTransform::scale (-sx, -sy).translated (W, s));         // top right
            bg.setOpacity (1.0f);
        }
    }
    g.drawImage (backdropCache, juce::Rectangle<float> (W, H));

    // The logo, top left (the compact window's top row has no room for it)
    if (! compact)
    {
        const auto& logoArt = ArtCache::get().logo;
        if (logoArt.isValid())
        {
            g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
            g.drawImage (logoArt, logoArea(), juce::RectanglePlacement::centred);
        }
    }

    // Footswitch plate (pedalboard strip behind the stomps and LINK switches) and the scene strip
    if (! compact || mini)
        drawPanel (g, footswitchArea, 12.0f, true);
    if (compact)
        return;

    g.setFont (font (13.0f));
    g.setColour (Colours::textFaint);
    g.drawText ("v" + juce::String (SWARMNESS_VERSION_LABEL), juce::Rectangle<float> (16.0f, H - 22.0f, 120.0f, 16.0f),
                juce::Justification::centredLeft, false);

}

//==============================================================================
void MainPanel::Mascot::paint (juce::Graphics& g)
{
    const auto& img = ArtCache::get().mascot[(size_t) juce::jlimit (0, 2, look.sheet)][(size_t) juce::jlimit (0, 5, look.frame)];
    if (! img.isValid())
        return;
    const auto r = getLocalBounds().toFloat();
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    // its silhouette as a hard shadow, then the bee
    g.drawImage (img, r.translated (2.0f, 3.0f).reduced (2.0f), juce::RectanglePlacement::centred, true);
    g.drawImage (img, r.reduced (2.0f).translated (-1.0f, -1.0f), juce::RectanglePlacement::centred);
}

void MainPanel::updateMascot (float inputPeak, float limiterGr)
{
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const float dt = mascotLastTick > 0.0 ? (float) juce::jlimit (0.0, 0.25, now - mascotLastTick) : 1.0f / 30.0f;
    mascotLastTick = now;
    mascotBrain.update (dt, inputPeak, limiterGr, ! compact && isShowing(), (float) getBaseWidth());
    const auto look = mascotBrain.look();

    // its seat: on the third chain card's lower edge (hidden in the compact window); a fly-by moves it off and back
    juce::Rectangle<int> where;
    if (! compact)
        if (const auto card = chainStrip.cardInPosition (2); ! card.isEmpty())
        {
            const float w = 54.0f, h = 50.0f;
            where = juce::Rectangle<float> (card.getRight() - w * 0.5f + (float) chainStrip.getX() + look.offset.x,
                                            card.getBottom() + 30.0f + (float) chainStrip.getY() - h + look.offset.y, w, h).toNearestInt();
        }
    mascot.setVisible (! where.isEmpty());
    if (where != mascot.getBounds())
        mascot.setBounds (where);
    if (look.sheet != mascot.look.sheet || look.frame != mascot.look.frame)
    {
        mascot.look = look;
        mascot.repaint();
    }
    else
        mascot.look = look;
}

//==============================================================================
bool MainPanel::handleUndoKey (const juce::KeyPress& key)
{
    const auto mods = key.getModifiers();
    if (! mods.isCommandDown())
        return false;
    const auto ch = juce::CharacterFunctions::toLowerCase (key.getTextCharacter() != 0 ? key.getTextCharacter() : (juce::juce_wchar) key.getKeyCode());
    auto& history = processor.getUndo();
    if (ch == 'z' && ! mods.isShiftDown() && history.canUndo())
        history.undo();
    else if (((ch == 'z' && mods.isShiftDown()) || ch == 'y') && history.canRedo())
        history.redo();
    else
        return false;   // nothing of ours: the host's own undo may want the key
    tick();
    return true;
}

void MainPanel::tick()
{
    auto& meters = processor.getMeters();
    const float inL = meters.input[0].exchange (0.0f), inR = meters.input[1].exchange (0.0f);
    inMeter .update (inL, inR);
    processor.setUiInputPeak (juce::jmax (inL, inR));
    outMeter.update (meters.output[0].exchange (0.0f), meters.output[1].exchange (0.0f));
    const float limiting = meters.limiterGr.exchange (0.0f);
    outMeter.setLimiting (limiting);
    loopButton.show (meters.loopState.load(), meters.loopPosition.load(), meters.loopSeconds.load());
    updateMascot (juce::jmax (inL, inR), limiting);

    // Octave LEDs also light when a stomp drags them in through LINK.
    const int pressed = paramOn (ParamIDs::atOn) ? meters.autoPressed.load() : 0;   // AUTO's step
    const bool venom = paramOn (ParamIDs::magicHold) || (pressed & FootswitchPattern::venom) != 0;
    const bool sting = paramOn (ParamIDs::stingHold) || (pressed & FootswitchPattern::sting) != 0;
    magicSwitch.setLitExternally ((pressed & FootswitchPattern::venom) != 0);
    stingSwitch.setLitExternally ((pressed & FootswitchPattern::sting) != 0);
    autoButton.setToggleState (paramOn (ParamIDs::atOn), juce::dontSendNotification);
    autoPanel.tick();
    oct1Switch.setLitExternally ((pressed & FootswitchPattern::shiftA) != 0 || (venom && paramOn (ParamIDs::linkOct1)) || (sting && paramOn (ParamIDs::stingShiftA)));
    oct2Switch.setLitExternally ((pressed & FootswitchPattern::shiftB) != 0 || (venom && paramOn (ParamIDs::linkOct2)) || (sting && paramOn (ParamIDs::stingShiftB)));
    // Footswitch captions follow the SHIFT intervals
    const int a = juce::roundToInt (state.getRawParameterValue (ParamIDs::shiftA)->load());
    const int b = juce::roundToInt (state.getRawParameterValue (ParamIDs::shiftB)->load());
    if (a != lastShiftA || b != lastShiftB)
    {
        lastShiftA = a;
        lastShiftB = b;
        oct1Switch.setCaption (ParamChoices::shiftCaption (a));
        oct2Switch.setCaption (ParamChoices::shiftCaption (b));
    }

    // UNDO / REDO follow the history (it lives in the processor and outlasts this editor)
    {
        auto& h = processor.getUndo();
        const auto u = h.undoLabel(), r = h.redoLabel();
        if (u != shownUndo || r != shownRedo || undoButton.isEnabled() != h.canUndo() || redoButton.isEnabled() != h.canRedo())
        {
            shownUndo = u;
            shownRedo = r;
            undoButton.setEnabled (h.canUndo());
            redoButton.setEnabled (h.canRedo());
            undoButton.setTooltip (h.canUndo() ? "UNDO: " + u + "   (Cmd/Ctrl+Z)" : juce::String ("UNDO: nothing to undo yet (Cmd/Ctrl+Z)"));
            redoButton.setTooltip (h.canRedo() ? "REDO: " + r + "   (Shift+Cmd/Ctrl+Z)" : juce::String ("REDO: nothing undone (Shift+Cmd/Ctrl+Z)"));
        }
    }
    presetBar.refresh();
    sceneBar.refresh();
    chainStrip.refresh();
    eqPage.tick();
    reverbPage.tick();
    delayPage.tick();
    modPage.tick();
    honeyView.tick();
    smokeView.tick();
    shiftView.tick();
    hiveView.tick();
    wingsView.tick();
    if (cabSection.isVisible())
        cabSection.tick();
    if (wasp.isVisible())
        wasp.tick();
    if (ampCab.isVisible())
        ampCab.tick();

    // MIDI learn: the control waiting for a message pulses
    const auto learning = processor.getMidiLearnParam();
    for (auto* f : { &oct1Switch, &oct2Switch, &magicSwitch, &stingSwitch, &bypassSwitch })
        f->setLearning (learning.isNotEmpty() && MidiLearnable::paramOf (*f) == learning);
    auto* target = learning.isNotEmpty() ? findLearnable (learning) : nullptr;
    if (target != nullptr && dynamic_cast<Footswitch*> (target) == nullptr)
    {
        learnMarker.setBounds (getLocalArea (target, target->getLocalBounds()).expanded (4));
        learnMarker.phase += 0.12f;
        learnMarker.setVisible (true);
        learnMarker.toFront (false);
        learnMarker.repaint();
    }
    else
    {
        learnMarker.setVisible (false);
    }

    learnButton.setButtonText (processor.isInputLearning() ? "PLAY..." : "LEARN");
}

//==============================================================================
SwarmnessAudioProcessorEditor::SwarmnessAudioProcessorEditor (SwarmnessAudioProcessor& p)
    : AudioProcessorEditor (&p), swarmProcessor (p), panel (p)
{
    setLookAndFeel (&lookAndFeel);
    addAndMakeVisible (panel);
    // Cmd/Ctrl+Z and Shift+Cmd/Ctrl+Z reach the editor while it has focus (keys the panel's children don't take)
    setWantsKeyboardFocus (true);

    setResizable (true, true);
    const float scale = juce::jlimit (0.7f, 2.0f, swarmProcessor.getUiScale());
    applyMode (scale);
    panel.onModeChanged = [this] { applyMode (juce::jlimit (0.7f, 2.0f, swarmProcessor.getUiScale())); };

    startTimerHz (30);
}

SwarmnessAudioProcessorEditor::~SwarmnessAudioProcessorEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void SwarmnessAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (Colours::background);
}

void SwarmnessAudioProcessorEditor::resized()
{
    const float scale = (float) getWidth() / (float) panel.getBaseWidth();
    panel.setTransform (juce::AffineTransform::scale (scale));
    panel.setBounds (0, 0, panel.getBaseWidth(), panel.getBaseHeight());
    swarmProcessor.setUiScale (scale);
}

//==============================================================================
void MainPanel::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu())
        return;
    for (auto* c = e.originalComponent; c != nullptr && c != this; c = c->getParentComponent())
    {
        const auto id = MidiLearnable::paramOf (*c);
        if (id.isNotEmpty())
        {
            showMidiMenu (id, c);
            return;
        }
    }
}

juce::Component* MainPanel::findLearnable (const juce::String& paramID)
{
    // visible here and in every parent up to the panel (isShowing() would also need the window on screen)
    auto visibleInPanel = [this] (juce::Component& c)
    {
        for (auto* p = &c; p != nullptr && p != this; p = p->getParentComponent())
            if (! p->isVisible())
                return false;
        return true;
    };
    std::function<juce::Component* (juce::Component&)> search = [&] (juce::Component& parent) -> juce::Component*
    {
        for (auto* child : parent.getChildren())
        {
            if (MidiLearnable::paramOf (*child) == paramID && visibleInPanel (*child))
                return child;
            if (auto* found = search (*child))
                return found;
        }
        return nullptr;
    };
    return search (*this);
}

void MainPanel::showMidiMenu (const juce::String& paramID, juce::Component* target, int value, int block)
{
    if (state.getParameter (paramID) != nullptr)
        midiMenu (paramID, value, block).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target));
}

juce::PopupMenu MainPanel::midiMenu (const juce::String& paramID, int value, int block)
{
    juce::PopupMenu menu;
    auto* param = state.getParameter (paramID);
    if (param == nullptr)
        return menu;
    auto& proc = processor;
    const bool isScene = paramID == ParamIDs::scene && value >= 0;
    const juce::String what = isScene ? "Scene " + ParamChoices::scenes[value] : param->getName (40);
    const auto bound = proc.describeMidiBinding (paramID, value);
    menu.addSectionHeader (what + (bound.isNotEmpty() ? "  -  MIDI: " + bound : juce::String ("  -  MIDI: not assigned")));
    if (proc.getMidiLearnParam() == paramID && proc.getMidiLearnValue() == value)
        menu.addItem ("Cancel MIDI Learn", [&proc] { proc.cancelMidiLearn(); });
    else
        menu.addItem (bound.isNotEmpty() ? "MIDI Learn another pedal / key / CC" : "MIDI Learn (press a pedal / key or move a CC)",
                      [&proc, paramID, value] { proc.startMidiLearn (paramID, value); });
    menu.addItem ("Clear MIDI", bound.isNotEmpty(), false, [&proc, paramID, value] { proc.clearMidiBindings (paramID, value); });
    menu.addSeparator();
    if (block >= 0)
    {
        // a block's settings travel through the clipboard: to another preset, scene or plug-in instance
        const juce::String name (Chain::names[block]);
        auto& pm = proc.getPresetManager();
        menu.addItem ("Copy " + name + " settings", [&pm, block] { juce::SystemClipboard::copyTextToClipboard (pm.copyBlock (block)); });
        const auto clip = juce::SystemClipboard::getTextFromClipboard();
        menu.addItem ("Paste " + name + " settings", PresetManager::clipboardHoldsBlock (clip, block), false,
                      [&pm, block, clip] { pm.pasteBlock (block, clip); });
        // block presets: the block as set in any factory preset, or saved by the user
        juce::PopupMenu fromFactory;
        for (const auto& src : pm.blockPresetSources (block))
            fromFactory.addItem (src, [&pm, block, src] { pm.applyBlockFromPreset (block, src); });
        menu.addSubMenu (name + " from a factory preset", fromFactory);
        juce::PopupMenu user;
        for (const auto& bp : pm.getUserBlockPresets (block))
        {
            juce::PopupMenu one;
            one.addItem ("Load", [&pm, block, bp] { pm.loadUserBlockPreset (block, bp); });
            one.addItem ("Delete", [&pm, block, bp] { pm.deleteUserBlockPreset (block, bp); });
            user.addSubMenu (bp, one);
        }
        if (user.getNumItems() > 0)
            user.addSeparator();
        juce::Component::SafePointer<MainPanel> safe (this);
        user.addItem ("Save " + name + " settings as...", [safe, block, name]
        {
            if (safe == nullptr) return;
            auto* w = new juce::AlertWindow ("Save " + name + " settings", "A name for these " + name + " settings:", juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", "", "Name");
            w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, block, w] (int r)
            {
                if (safe == nullptr || r != 1)
                    return;
                const auto wanted = PresetManager::sanitiseName (w->getTextEditorContents ("name"));
                auto save = [safe, block, wanted]
                {
                    if (! safe->processor.getPresetManager().saveUserBlockPreset (block, wanted))
                        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Save settings", "They could not be saved.");
                };
                if (wanted.isEmpty())
                    return;
                if (safe->processor.getPresetManager().getUserBlockPresets (block).contains (wanted, true))
                    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Save settings",
                                                        "\"" + wanted + "\" already exists. Replace it?", "Replace", "Cancel", safe.getComponent(),
                                                        juce::ModalCallbackFunction::create ([safe, save] (int replace) { if (replace == 1 && safe != nullptr) save(); }));
                else
                    save();
            }), true);
        });
        menu.addSubMenu (name + " presets of yours", user);
        menu.addSeparator();
    }
    if (isScene)
    {
        auto& pm = proc.getPresetManager();
        const int current = pm.getCurrentScene();
        menu.addItem ("Copy scene " + ParamChoices::scenes[current] + " here", value != current, false,
                      [&pm, value] { pm.copyCurrentSceneTo (value); });
        juce::Component::SafePointer<MainPanel> safeScene (this);
        menu.addItem ("Rename scene " + ParamChoices::scenes[value] + "...", [safeScene, value] { if (safeScene != nullptr) safeScene->renameScene (value); });
        menu.addItem ("Scene pedal: selects this scene on every press", false, false, nullptr);
    }
    else
    {
        const bool isSwitch = dynamic_cast<juce::AudioParameterBool*> (param) != nullptr;
        const bool isChoice = dynamic_cast<juce::AudioParameterChoice*> (param) != nullptr;
        const bool isFootswitch = isFootswitchParameter (paramID);
        if (paramID == ParamIDs::atOn)
            menu.addItem ("AUTO on", true, param->getValue() >= 0.5f,
                          [param] { param->beginChangeGesture(); param->setValueNotifyingHost (param->getValue() >= 0.5f ? 0.0f : 1.0f); param->endChangeGesture(); });
        if (paramID == ParamIDs::magicHold || paramID == ParamIDs::stingHold)
            addStompWiring (menu, paramID == ParamIDs::magicHold);
        // the output FREEZE / STOP times (also automatable parameters)
        auto addTimes = [&] (const char* id, const juce::String& title, std::initializer_list<float> choices)
        {
            if (auto* p = state.getParameter (id))
            {
                juce::PopupMenu times;
                const float now = p->convertFrom0to1 (p->getValue());
                for (float t : choices)
                    times.addItem (juce::String (t, 1) + " s", true, std::abs (now - t) < 0.05f,
                                   [p, t] { p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 (t)); p->endChangeGesture(); });
                menu.addSubMenu (title + "  (" + juce::String (now, 1) + " s)", times);
            }
        };
        if (paramID == ParamIDs::outStop)
        {
            addTimes (ParamIDs::outStopTime, "Fall - time to a halt", { 0.2f, 0.4f, 0.7f, 1.0f, 1.5f, 2.5f });
            addTimes (ParamIDs::outStopRise, "Rise - time back up", { 0.2f, 0.4f, 0.7f, 1.0f, 1.5f, 2.5f });
            menu.addSeparator();
        }
        if (paramID == ParamIDs::outFreeze)
        {
            addTimes (ParamIDs::outFreezeRelease, "Release - the pad fading out", { 0.3f, 0.6f, 1.0f, 2.0f, 4.0f, 8.0f });
            menu.addSeparator();
        }
        menu.addItem (isFootswitch ? "Footswitch: follows MOMENTARY (held = on) / LATCH (press = on / off)"
                      : isSwitch   ? "Switch: every press toggles it - one pedal can drive several switches"
                      : isChoice   ? "Selector: every press steps to the next option"
                                   : "Knob: follows the CC value (0..127)", false, false, nullptr);
    }
    return menu;
}

juce::Rectangle<float> MainPanel::logoArea() const
{
    // the whole logo in the header band: left of the preset bar, above the chain (it used to hang over the first tiles)
    const auto& art = ArtCache::get().logo;
    const float aspect = art.isValid() ? (float) art.getWidth() / (float) art.getHeight() : 660.0f / 284.0f;
    const juce::Rectangle<float> band (6.0f, 3.0f, (float) presetBar.getX() - 16.0f, (float) chainStrip.getY() - 7.0f);
    const float h = juce::jmin (band.getHeight(), band.getWidth() / aspect);
    return { band.getX(), band.getCentreY() - h * 0.5f, h * aspect, h };
}

bool MainPanel::blockEngaged (int block) const
{
    return (processor.getMeters().engagedBlocks.load (std::memory_order_relaxed) & (1u << block)) != 0;
}

void MainPanel::addStompWiring (juce::PopupMenu& menu, bool venom)
{
    using namespace ParamIDs;
    const int scene = processor.getPresetManager().getCurrentScene();
    menu.addSectionHeader (juce::String (venom ? "VENOM" : "STING") + " engages while held  (scene " + ParamChoices::scenes[scene] + ")");
    auto toggleItem = [&] (const char* id, const juce::String& name)
    {
        if (auto* p = state.getParameter (id))
            menu.addItem (name, true, p->getValue() >= 0.5f, [p] { p->beginChangeGesture(); p->setValueNotifyingHost (p->getValue() >= 0.5f ? 0.0f : 1.0f); p->endChangeGesture(); });
    };
    toggleItem (venom ? linkOct1 : stingShiftA, "SHIFT A");
    toggleItem (venom ? linkOct2 : stingShiftB, "SHIFT B");
    auto choiceItem = [&] (const char* id, const juce::String& name)
    {
        auto* p = state.getParameter (id);
        if (p == nullptr) return;
        const int current = juce::roundToInt (p->convertFrom0to1 (p->getValue()));
        juce::PopupMenu sub;
        static const char* labels[] { "-  (its own power LED)", "On while held", "Off while held" };
        for (int a = 0; a < 3; ++a)
            sub.addItem (labels[a], true, current == a, [p, a] { p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 ((float) a)); p->endChangeGesture(); });
        menu.addSubMenu (name + (current == 1 ? "  -  On" : current == 2 ? "  -  Off" : juce::String()), sub, true, nullptr, current != 0);
    };
    for (int b : { Chain::honey, Chain::smoke, Chain::pitch, Chain::drive, Chain::amp, Chain::cab, Chain::swarm, Chain::wings, Chain::comb, Chain::carve,
                   Chain::haunt, Chain::crypt })
        choiceItem (venom ? venomBlock[b] : stingBlock[b], juce::String (Chain::names[b]) + (b == Chain::pitch ? " (+ self-oscillation)" : ""));
    choiceItem (venom ? venomDlHold : stingDlHold, "HAUNT HOLD (endless repeat)");
    choiceItem (venom ? venomWgHold : stingWgHold, "WINGS HOLD (stutter the last slice)");
    choiceItem (venom ? venomSwDeep : stingSwDeep, "SWARM DEEP / FAST (rotary speed, through-zero...)");
    choiceItem (venom ? venomFreeze : stingFreeze, "CRYPT FREEZE");
    choiceItem (venom ? venomOutFreeze : stingOutFreeze, "OUTPUT FREEZE (the whole signal)");
    choiceItem (venom ? venomOutStop : stingOutStop, "OUTPUT STOP (tape stop of everything)");
    toggleItem (venom ? venomLoop : stingLoop, "LOOP's button (tap: rec / play / overdub; double: stop; hold: clear)");
    menu.addSeparator();
}

void MainPanel::renameScene (int k)
{
    auto& pm = processor.getPresetManager();
    auto* w = new juce::AlertWindow ("Scene " + ParamChoices::scenes[k], "A name for this scene (VERSE, CHORUS, BREAKDOWN, LEAD...):",
                                     juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("name", pm.getSceneName (k), "Name");
    if (auto* ed = w->getTextEditor ("name"))
        ed->setInputRestrictions (PresetManager::kMaxSceneName);
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<MainPanel> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, k, w] (int r)
    {
        if (safe != nullptr && r == 1)
        {
            safe->processor.getPresetManager().setSceneName (k, w->getTextEditorContents ("name"));
            safe->sceneBar.refresh();
        }
    }), true);
}

void MainPanel::refreshLicence()
{
    auto& l = processor.getLicence();
    switch (l.getState())
    {
        case Licence::State::activated: licenceButton.setVisible (false); break;
        case Licence::State::trial:
            licenceButton.setVisible (true);
            licenceButton.setButtonText ("TRIAL  -  " + juce::String (l.trialDaysLeft()) + (l.trialDaysLeft() == 1 ? " DAY LEFT" : " DAYS LEFT"));
            break;
        case Licence::State::expired:
            licenceButton.setVisible (true);
            licenceButton.setButtonText ("TRIAL OVER  -  ACTIVATE");
            break;
    }
    licencePanel.refresh();
}

MainPanel::LicencePanel::LicencePanel (SwarmnessAudioProcessor& p) : processor (p)
{
    setInterceptsMouseClicks (true, true);
    keyEditor.setTextToShowWhenEmpty ("paste your licence key here", Colours::textFaint);
    keyEditor.setFont (font (16.0f));
    keyEditor.setJustification (juce::Justification::centredLeft);
    addAndMakeVisible (keyEditor);
    for (auto* b : { &activateButton, &deactivateButton, &buyButton, &closeButton })
        addAndMakeVisible (b);
    activateButton.onClick = [this]
    {
        status = "Contacting the store...";
        repaint();
        juce::Component::SafePointer<LicencePanel> safe (this);
        if (! processor.getLicence().activate (keyEditor.getText(), [safe] { if (safe != nullptr) safe->refresh(); }))
            refresh();
    };
    deactivateButton.onClick = [this]
    {
        status = "Contacting the store...";
        repaint();
        juce::Component::SafePointer<LicencePanel> safe (this);
        if (! processor.getLicence().deactivate ([safe] { if (safe != nullptr) safe->refresh(); }))
            refresh();
    };
    buyButton.onClick = [] { juce::URL (Licence::kStoreUrl).launchInDefaultBrowser(); };
    closeButton.onClick = [this] { setVisible (false); };
}

void MainPanel::LicencePanel::refresh()
{
    auto& l = processor.getLicence();
    const bool activated = l.getState() == Licence::State::activated;
    keyEditor.setVisible (! activated);
    activateButton.setVisible (! activated);
    activateButton.setEnabled (! l.isBusy());
    deactivateButton.setVisible (activated);
    deactivateButton.setEnabled (! l.isBusy());
    buyButton.setVisible (! activated);
    if (! l.isBusy())
        status = l.getMessage();
    repaint();
}

void MainPanel::LicencePanel::resized()
{
    card = getLocalBounds().toFloat().withSizeKeepingCentre (560.0f, 300.0f);
    auto r = card.reduced (28.0f, 24.0f).toNearestInt();
    r.removeFromTop (110);
    keyEditor.setBounds (r.removeFromTop (34));
    r.removeFromTop (14);
    auto buttons = r.removeFromTop (34);
    activateButton.setBounds (buttons.removeFromLeft (150));
    deactivateButton.setBounds (activateButton.getBounds());
    buttons.removeFromLeft (10);
    buyButton.setBounds (buttons.removeFromLeft (170));
    closeButton.setBounds (buttons.removeFromRight (100));
}

void MainPanel::LicencePanel::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black.withAlpha (0.82f));
    Theme::drawPanel (g, card, 12.0f);
    auto r = card.reduced (28.0f, 24.0f);
    auto& l = processor.getLicence();

    g.setFont (displayFont (30.0f));
    const auto titleArea = r.removeFromTop (34.0f);
    g.setGradientFill (honeyGradient (titleArea));
    const juce::String title = l.getState() == Licence::State::activated ? "Licensed" : l.getState() == Licence::State::trial ? "Trial" : "Trial over";
    g.drawText (headingText (title), titleArea, juce::Justification::centredLeft, false);
    r.removeFromTop (8.0f);

    g.setFont (font (14.5f));
    g.setColour (Colours::text);
    juce::String body;
    switch (l.getState())
    {
        case Licence::State::activated:
            body = "Swarmness is activated on this machine (key " + l.getKey().substring (0, 8) + "...). "
                   "DEACTIVATE frees the activation for another computer.";
            break;
        case Licence::State::trial:
            body = "Everything works for " + juce::String (Licence::kTrialDays) + " days from the first run - " + juce::String (l.trialDaysLeft())
                 + (l.trialDaysLeft() == 1 ? " day" : " days") + " left. A licence key from the store keeps it going; "
                   "one key activates up to three of your computers.";
            break;
        case Licence::State::expired:
            body = "The " + juce::String (Licence::kTrialDays) + "-day trial is over: the plug-in now passes your signal through untouched. "
                   "Paste a licence key to carry on - one key activates up to three of your computers.";
            break;
    }
    g.drawFittedText (body, r.removeFromTop (60.0f).toNearestInt(), juce::Justification::topLeft, 3, 0.9f);
    g.setFont (font (13.0f));
    g.setColour (status.startsWith ("Activated") || status.startsWith ("Deactivated") ? Colours::accentBright : Colours::textDim);
    g.drawFittedText (status, card.reduced (28.0f, 24.0f).removeFromBottom (24.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.9f);
}

void MainPanel::LearnMarker::paint (juce::Graphics& g)
{
    const float a = 0.45f + 0.4f * std::sin (phase);
    g.setColour (Colours::accentBright.withAlpha (a));
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.5f), 8.0f, 2.5f);
}

void SwarmnessAudioProcessorEditor::applyMode (float scale)
{
    // full view, PLAY or the compact window: each its own size (the aspect ratio follows)
    const int w = panel.getBaseWidth(), h = panel.getBaseHeight();
    setResizeLimits ((int) (w * 0.7), (int) (h * 0.7), w * 2, h * 2);
    if (auto* c = getConstrainer())
        c->setFixedAspectRatio ((double) w / (double) h);
    setSize (juce::roundToInt ((float) w * scale), juce::roundToInt ((float) h * scale));
    resized();
}
